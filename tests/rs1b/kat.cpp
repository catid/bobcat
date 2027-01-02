/*
 * Bobcat (BOBCAT_2.0) — Section 3.2 RS1B & QR-Header KATs, 155/125 Glare, & B=4096 PROT_READ Atomicity
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/soft_decision.h"
#include "verify/cell_registry.hpp"
#include "../verify/prng_sha256.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <atomic>
#include <thread>
#include <vector>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);  \
            return 1;                                                             \
        }                                                                         \
    } while (0)

namespace {

static void hex_to_bytes(const char *hex, uint8_t *out, size_t nbytes) noexcept {
    auto nib = [](char c) noexcept -> uint8_t {
        if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
        if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + (c - 'A'));
        return 0u;
    };
    for (size_t i = 0u; i < nbytes; ++i) {
        out[i] = static_cast<uint8_t>((nib(hex[2u * i]) << 4u) | nib(hex[2u * i + 1u]));
    }
}

struct ReadOnlyPageSpan {
    uint8_t *base = nullptr;
    size_t map_bytes = 0u;

    bool alloc_ro(size_t min_bytes, uint8_t fill_byte) noexcept {
        const long ps = ::sysconf(_SC_PAGESIZE);
        if (ps <= 0) return false;
        const size_t page = static_cast<size_t>(ps);
        map_bytes = ((min_bytes + page - 1u) / page) * page;
        void *p = ::mmap(nullptr, map_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) {
            return false;
        }
        std::memset(p, fill_byte, map_bytes);
        if (::mprotect(p, map_bytes, PROT_READ) != 0) {
            ::munmap(p, map_bytes);
            return false;
        }
        base = static_cast<uint8_t *>(p);
        return true;
    }

    ~ReadOnlyPageSpan() {
        if (base != nullptr) {
            ::munmap(base, map_bytes);
        }
    }
};

} // namespace

int main() {
    std::vector<uint8_t> ws_vec(2 * 1024 * 1024);
    uint8_t *ws64 = reinterpret_cast<uint8_t *>(
        (reinterpret_cast<uintptr_t>(ws_vec.data()) + 63u) & ~uintptr_t{63u});

    // -------------------------------------------------------------------------
    // 1. Section 3.2 Six Exact Smoke Vectors across ALL active host ISAs
    // -------------------------------------------------------------------------
    struct SmokeVec {
        uint32_t poly;
        uint32_t basis;
        uint32_t fcr;
        uint32_t prim;
        uint32_t r;
        const char *exp_hex;
    };
    static const SmokeVec kSmokes[6] = {
        { 0x11Du, BOBCAT_BASIS_POLY,       0u,   1u,  7u,  "7f7a9aa40b4475" },
        { 0x11Du, BOBCAT_BASIS_POLY,       0u,   1u,  2u,  "0302" },
        { 0x11Du, BOBCAT_BASIS_POLY,       1u,   1u,  30u, "b5ff52e4454a6eaed2697643ad678b15d241e9f2e9494b6f75b074994559" },
        { 0x12Du, BOBCAT_BASIS_POLY,       1u,   1u,  24u, "c13260b8b50c7cfeac05159bdffbc59b15b0276dcd58be34" },
        { 0x187u, BOBCAT_BASIS_POLY,       112u, 11u, 32u, "5b7f56101e0deb61a5082a3656ab207120ab56362a08a561eb0d1e10567f5b01" },
        { 0x187u, BOBCAT_BASIS_CCSDS_DUAL, 112u, 11u, 32u, "660827f283411b8b28e61fad2759c879c85927ad1fe6288b1b4183f227086601" },
    };

    for (uint32_t isa = BOBCAT_ISA_AUTO; isa <= BOBCAT_ISA_NEON; ++isa) {
        bobcat_context_t ctx{};
        if (bobcat_context_init(&ctx, static_cast<bobcat_isa_t>(isa), 0u) != BOBCAT_OK) {
            continue;
        }
        for (size_t s = 0u; s < 6u; ++s) {
            const SmokeVec &sv = kSmokes[s];
            const uint32_t k = 16u;
            const uint32_t n = k + sv.r;

            bobcat_rs1b_params_t p{};
            p.n = n;
            p.k = k;
            p.polynomial = sv.poly;
            p.fcr = sv.fcr;
            p.prim = sv.prim;
            p.basis = sv.basis;
            p.soft_mode = 0u;

            size_t req_ws = 0u;
            CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &req_ws) == BOBCAT_OK);
            // Section 2.5 normative check: R(1*(n+64)) + 524288
            const size_t exp_ws = (((static_cast<size_t>(n) + 64u) + 63u) & ~size_t{63u}) + 524288u;
            CHECK(req_ws == exp_ws);

            uint8_t msg[16] = {};
            msg[k - 1u] = 0x01u;
            uint8_t cw[64] = {};

            // 1 byte short on workspace MUST fail closed!
            CHECK(bobcat_rs1b_encode(&ctx, &p, 1u, { msg, k }, { ws64, req_ws - 1u }, { cw, n }) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
            CHECK(bobcat_rs1b_encode(&ctx, &p, 1u, { msg, k }, { ws64, req_ws }, { cw, n }) == BOBCAT_OK);

            uint8_t exp_par[32] = {};
            hex_to_bytes(sv.exp_hex, exp_par, sv.r);
            CHECK(std::memcmp(cw, msg, k) == 0);
            CHECK(std::memcmp(cw + k, exp_par, sv.r) == 0);
        }
    }

    bobcat_context_t ctx{};
    CHECK(bobcat_context_init(&ctx, BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);

    // Exercise the analytic fast path on a real codeword, including a
    // zero-valued erased symbol that leaves every syndrome zero.
    {
        bobcat_rs1b_params_t p{};
        p.n = 44u;
        p.k = 28u;
        p.polynomial = 0x11du;
        p.prim = 1u;
        p.basis = BOBCAT_BASIS_POLY;
        p.soft_mode = BOBCAT_RS_GMD_CHASE;
        size_t need = 0;
        CHECK(bobcat_rs1b_workspace_bytes(&p, 1u, &need) == BOBCAT_OK);
        CHECK(need <= ws_vec.size() - 63u);
        uint8_t message[28] = {0x13, 0, 0x57, 0xbc}, wire[44]{};
        CHECK(bobcat_rs1b_encode(&ctx, &p, 1u, {message, sizeof(message)}, {ws64, need},
                                 {wire, sizeof(wire)}) == BOBCAT_OK);
        bobcat_verify_policy_t policy{};
        CHECK(bobcat_verify_policy_init(&policy) == BOBCAT_OK);
        policy.tail_mode = BOBCAT_TAIL_ANALYTIC;
        policy.required_checks = BOBCAT_CHECK_SYNDROME | BOBCAT_CHECK_REENCODE;
        policy.odds_bits = 10u;
        alignas(64) int16_t soft[352];
        for (unsigned i = 0; i < 352; ++i)
            soft[i] = (wire[i / 8] & (128u >> (i % 8))) ? -4096 : 4096;
        const bobcat_rx_t rx{&policy, {soft, 352u, 16u}, {}};
        uint8_t erasures[44]{};
        for (int mode : {0, 1, 2}) {
            erasures[1] = mode == 1 ? 0xffu : 0u;
            if (mode == 2) soft[351] = static_cast<int16_t>(-soft[351]);
            uint8_t received[44]{};
            bobcat_soft_result_t report{};
            const bobcat_ro_t erased = mode == 1 ? bobcat_ro_t{erasures, 44u} : bobcat_ro_t{};
            const auto result = bobcat_rs1b_decode_soft(&ctx, &p, &rx, 1u, erased, {ws64, need},
                                                        {received, 44u}, &report, 1u);
            CHECK(result == BOBCAT_OK);
            CHECK(report.verify.accepted && report.trials == 1u);
            CHECK(std::memcmp(wire, received, sizeof(wire)) == 0);
        }
    }

    // -------------------------------------------------------------------------
    // 2. QR Format (0..31) & QR Version (7..40) Soft-ML KATs + Tie Non-Mutation
    // -------------------------------------------------------------------------
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_verify_policy_init(&pol) == BOBCAT_OK);
    pol.odds_bits = 10u;

    for (uint32_t prof = BOBCAT_SHORT_QR_FORMAT; prof <= BOBCAT_SHORT_QR_VERSION; ++prof) {
        bobcat_golay_short_params_t qp{};
        qp.profile = prof;
        qp.algorithm = BOBCAT_SHORT_ML;
        qp.copies = 2u;

        size_t qws = 0u;
        CHECK(bobcat_golay_short_workspace_bytes(&qp, &qws) == BOBCAT_OK);
        CHECK(qws == 524288u);

        const uint32_t wlen = (prof == BOBCAT_SHORT_QR_FORMAT) ? 15u : 18u;
        const uint32_t start_v = (prof == BOBCAT_SHORT_QR_FORMAT) ? 0u : 7u;
        const uint32_t end_v = (prof == BOBCAT_SHORT_QR_FORMAT) ? 31u : 40u;

        for (uint32_t v = start_v; v <= end_v; ++v) {
            uint32_t wbits = 0u;
            if (prof == BOBCAT_SHORT_QR_FORMAT) {
                uint32_t sh = v << 10u;
                uint32_t rem = sh;
                for (int b = 14; b >= 10; --b) {
                    if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
                        rem ^= (0x537u << (static_cast<uint32_t>(b) - 10u));
                    }
                }
                wbits = (sh ^ rem) ^ 0x5412u;
                if (v == 0u) CHECK(wbits == 0x5412u);
            } else {
                uint32_t sh = v << 12u;
                uint32_t rem = sh;
                for (int b = 17; b >= 12; --b) {
                    if (((rem >> static_cast<uint32_t>(b)) & 1u) != 0u) {
                        rem ^= (0x1f25u << (static_cast<uint32_t>(b) - 12u));
                    }
                }
                wbits = sh ^ rem;
                if (v == 7u) CHECK(wbits == 0x07c94u);
            }

            // Build 2-copy soft Q8 LLRs with 1 bit error in copy 0 and 1 disjoint bit error in copy 1
            // (28 clean bits at 6.0 bits LLR + 2 weak wrong-sign bits at 0.5 bits LLR -> E_NP = 21.8 >= 20 bits!)
            alignas(64) int16_t llrs[36] = {};
            for (uint32_t c = 0u; c < 2u; ++c) {
                for (uint32_t j = 0u; j < wlen; ++j) {
                    const uint32_t bit = (wbits >> (wlen - 1u - j)) & 1u;
                    llrs[c * wlen + j] = (bit == 0u) ? static_cast<int16_t>(1536) : static_cast<int16_t>(-1536);
                }
            }
            llrs[2] = static_cast<int16_t>(-llrs[2] / 12);
            llrs[wlen + 9] = static_cast<int16_t>(-llrs[wlen + 9] / 12);

            bobcat_rx_t rx{};
            rx.policy = &pol;
            rx.data.data = llrs;
            rx.data.count = 2u * wlen;
            rx.data.width = 16u;

            uint8_t out_val = 0xEEu;
            bobcat_soft_result_t rep{};
            CHECK(bobcat_golay_short_decode_soft(&ctx, &qp, &rx, { ws64, qws - 1u }, { &out_val, 1u }, &rep) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);
            CHECK(out_val == 0xEEu);

            CHECK(bobcat_golay_short_decode_soft(&ctx, &qp, &rx, { ws64, qws }, { &out_val, 1u }, &rep) == BOBCAT_OK);
            const uint8_t exp_packed = static_cast<uint8_t>((prof == BOBCAT_SHORT_QR_FORMAT) ? (v << 3u) : (v << 2u));
            CHECK(out_val == exp_packed);
            CHECK(rep.verify.accepted == 1u);
            CHECK(rep.kind == BOBCAT_SOFT_ML_CONFIRMED);
            CHECK(rep.corrected == 2u);
        }

        // Equal opposite signs across the two copies -> exact 0 sum LLR tie -> MUST reject without writing!
        alignas(64) int16_t tie_llrs[36] = {};
        for (uint32_t j = 0u; j < wlen; ++j) {
            tie_llrs[j] = 1024;
            tie_llrs[wlen + j] = -1024;
        }
        bobcat_rx_t tie_rx{};
        tie_rx.policy = &pol;
        tie_rx.data.data = tie_llrs;
        tie_rx.data.count = 2u * wlen;
        tie_rx.data.width = 16u;

        ReadOnlyPageSpan ro_val{}, ro_rep{};
        CHECK(ro_val.alloc_ro(64u, 0x77u));
        CHECK(ro_rep.alloc_ro(sizeof(bobcat_soft_result_t), 0x88u));
        CHECK(bobcat_golay_short_decode_soft(
            &ctx, &qp, &tie_rx, { ws64, qws },
            { ro_val.base, 1u }, reinterpret_cast<bobcat_soft_result_t *>(ro_rep.base)) == BOBCAT_ERR_REJECTED_UNVERIFIED);
    }

    // -------------------------------------------------------------------------
    // 3. libcimbar RS(155,125) RS_BIT_ERASURES Glare Solver (1, 160, 192 bits + 0/193 reject)
    // -------------------------------------------------------------------------
    {
        bobcat_rs1b_params_t gp{};
        gp.n = 155u;
        gp.k = 125u;
        gp.polynomial = 0x11Du;
        gp.fcr = 1u;
        gp.prim = 1u;
        gp.basis = BOBCAT_BASIS_POLY;
        gp.soft_mode = BOBCAT_RS_BIT_ERASURES;

        size_t gws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&gp, 1u, &gws) == BOBCAT_OK);

        uint8_t msg[125];
        for (uint32_t i = 0u; i < 125u; ++i) {
            msg[i] = static_cast<uint8_t>((i * 37u + 19u) & 0xFFu);
        }
        uint8_t cw[155] = {};
        CHECK(bobcat_rs1b_encode(&ctx, &gp, 1u, { msg, 125u }, { ws64, gws }, { cw, 155u }) == BOBCAT_OK);

        alignas(64) int16_t llrs[155 * 8];
        for (uint32_t j = 0u; j < 155u; ++j) {
            for (uint32_t b = 0u; b < 8u; ++b) {
                const uint32_t bit = (cw[j] >> (7u - b)) & 1u;
                llrs[8u * j + b] = (bit == 0u) ? static_cast<int16_t>(5632) : static_cast<int16_t>(-5632);
            }
        }

        uint8_t er160_cal[155] = {};
        for (uint32_t b = 0u; b < 20u; ++b) er160_cal[b] = 0xFFu;
        bobcat_verify_policy_t cell_pol = pol;
        cell_pol.tail_mode = BOBCAT_TAIL_CELL;
        cell_pol.calibration_id = bobcat::verify::bind_calibrated_cell_at_floor(bobcat::verify::make_rs1b_cell_tag(gp, 160u, er160_cal), &cell_pol);
        CHECK(cell_pol.calibration_id != 0u);

        // (a) Calibrated 160-bit contiguous burst erasure mask succeeds under BOBCAT_TAIL_CELL
        {
            alignas(64) int16_t rx_cell_llrs[155 * 8];
            for (size_t bi = 0u; bi < 155u * 8u; ++bi) {
                rx_cell_llrs[bi] = (llrs[bi] > 0) ? static_cast<int16_t>(1536) : static_cast<int16_t>(-1536);
            }
            for (uint32_t u = 0u; u < 160u; ++u) rx_cell_llrs[u] = static_cast<int16_t>(-rx_cell_llrs[u]);
            bobcat_rx_t rx{};
            rx.policy = &cell_pol;
            rx.data = { rx_cell_llrs, 155u * 8u, 16u };
            uint8_t rec_cw[155] = {};
            bobcat_soft_result_t rep{};
            CHECK(bobcat_rs1b_decode_soft(
                &ctx, &gp, &rx, 1u, { er160_cal, 155u },
                { ws64, gws }, { rec_cw, 155u }, &rep, 1u) == BOBCAT_OK);
            CHECK(std::memcmp(rec_cw, cw, 155u) == 0);
            CHECK(rep.verify.accepted == 1u);
            CHECK(rep.verify.residual_rank == 240u - 160u);
            CHECK((rep.verify.flags & (BOBCAT_V_ERASURE | BOBCAT_V_CALIBRATED)) == (BOBCAT_V_ERASURE | BOBCAT_V_CALIBRATED));
        }

        // (b) Arbitrary strided glare counts {1, 160, 192} recover under BOBCAT_TAIL_ANALYTIC and
        // MUST fail closed with BOBCAT_ERR_CALIBRATION under BOBCAT_TAIL_CELL ()!
        static const uint32_t kGlareCounts[3] = { 1u, 160u, 192u };
        for (size_t gi = 0u; gi < 3u; ++gi) {
            const uint32_t e_bits = kGlareCounts[gi];
            uint8_t er_mask[155] = {};
            alignas(64) int16_t rx_llrs[155 * 8];
            std::memcpy(rx_llrs, llrs, sizeof(llrs));
            for (uint32_t u = 0u; u < e_bits; ++u) {
                const uint32_t bit_pos = (u * 5u + 11u) % (155u * 8u);
                er_mask[bit_pos >> 3u] |= static_cast<uint8_t>(1u << (7u - (bit_pos & 7u)));
                rx_llrs[bit_pos] = static_cast<int16_t>(-rx_llrs[bit_pos]);
            }
            {
                bobcat_rx_t rx{};
                rx.policy = &pol;
                rx.data = { rx_llrs, 155u * 8u, 16u };
                uint8_t rec_cw[155] = {};
                bobcat_soft_result_t rep{};
                CHECK(bobcat_rs1b_decode_soft(
                    &ctx, &gp, &rx, 1u, { er_mask, 155u },
                    { ws64, gws }, { rec_cw, 155u }, &rep, 1u) == BOBCAT_OK);
                CHECK(std::memcmp(rec_cw, cw, 155u) == 0);
                CHECK(rep.verify.accepted == 1u);
                CHECK(rep.verify.residual_rank == 240u - e_bits);
                CHECK((rep.verify.flags & BOBCAT_V_ERASURE) != 0u);
            }
            {
                bobcat_rx_t rx{};
                rx.policy = &cell_pol;
                rx.data = { rx_llrs, 155u * 8u, 16u };
                uint8_t rec_cw[155] = {};
                bobcat_soft_result_t rep{};
                CHECK(bobcat_rs1b_decode_soft(
                    &ctx, &gp, &rx, 1u, { er_mask, 155u },
                    { ws64, gws }, { rec_cw, 155u }, &rep, 1u) == BOBCAT_ERR_CALIBRATION);
            }
        }

        // 0 erased bits and 193 erased bits MUST reject with INVALID_ARG!
        uint8_t er0[155] = {};
        uint8_t er193[155] = {};
        for (uint32_t b = 0u; b < 24u; ++b) er193[b] = 0xFFu;
        er193[24] = 0x80u; // 24*8 + 1 = 193 bits
        bobcat_rx_t rx{};
        rx.policy = &pol;
        rx.data.data = llrs;
        rx.data.count = 155u * 8u;
        rx.data.width = 16u;
        uint8_t dummy_cw[155] = {};
        bobcat_soft_result_t dummy_rep{};
        CHECK(bobcat_rs1b_decode_soft(&ctx, &gp, &rx, 1u, { er0, 155u }, { ws64, gws }, { dummy_cw, 155u }, &dummy_rep, 1u) == BOBCAT_ERR_INVALID_ARG);
        CHECK(bobcat_rs1b_decode_soft(&ctx, &gp, &rx, 1u, { er193, 155u }, { ws64, gws }, { dummy_cw, 155u }, &dummy_rep, 1u) == BOBCAT_ERR_INVALID_ARG);
    }

    // -------------------------------------------------------------------------
    // 4. B = 4096 Last-Lane Failure Atomic Batch Test under PROT_READ mprotect!
    // -------------------------------------------------------------------------
    {
        bobcat_rs1b_params_t bp{};
        bp.n = 26u;
        bp.k = 19u;
        bp.polynomial = 0x11Du;
        bp.fcr = 0u;
        bp.prim = 1u;
        bp.basis = BOBCAT_BASIS_POLY;
        bp.soft_mode = 0u;

        static constexpr size_t kMaxB = 4096u;
        size_t bws = 0u;
        CHECK(bobcat_rs1b_workspace_bytes(&bp, kMaxB, &bws) == BOBCAT_OK);
        std::vector<uint8_t> big_ws_vec(bws + 128u, 0xDEu); // Poison workspace with 0xDE!
        uint8_t *big_ws = reinterpret_cast<uint8_t *>(
            (reinterpret_cast<uintptr_t>(big_ws_vec.data()) + 63u) & ~uintptr_t{63u});

        std::vector<uint8_t> msgs(kMaxB * bp.k);
        for (size_t i = 0u; i < msgs.size(); ++i) {
            msgs[i] = static_cast<uint8_t>((i * 131u + 7u) & 0xFFu);
        }
        std::vector<uint8_t> cws(kMaxB * bp.n);
        CHECK(bobcat_rs1b_encode(
            &ctx, &bp, kMaxB,
            { msgs.data(), msgs.size() },
            { big_ws, bws },
            { cws.data(), cws.size() }) == BOBCAT_OK);

        // Corrupt 3 bytes (within radius t=3 for r=7) in words 0..4094, and 4 bytes (> radius!) in word 4095!
        std::vector<uint8_t> rx_bad = cws;
        for (size_t w = 0u; w + 1u < kMaxB; ++w) {
            rx_bad[w * bp.n + 0u] ^= 0x55u;
            rx_bad[w * bp.n + 7u] ^= 0xAAu;
            rx_bad[w * bp.n + 25u] ^= 0x0Fu;
        }
        const size_t last = kMaxB - 1u;
        rx_bad[last * bp.n + 0u] ^= 0x11u;
        rx_bad[last * bp.n + 3u] ^= 0x22u;
        rx_bad[last * bp.n + 9u] ^= 0x44u;
        rx_bad[last * bp.n + 15u] ^= 0x88u;

        ReadOnlyPageSpan ro_out_cw{}, ro_out_rep{};
        CHECK(ro_out_cw.alloc_ro(kMaxB * bp.n, 0x33u));
        CHECK(ro_out_rep.alloc_ro(kMaxB * sizeof(bobcat_hard_result_t), 0x44u));

        // Any partial batch write before lane 4095 fails would trigger hardware SIGSEGV!
        CHECK(bobcat_rs1b_decode(
            &ctx, &bp, kMaxB,
            { rx_bad.data(), rx_bad.size() }, { nullptr, 0u },
            { big_ws, bws },
            { ro_out_cw.base, kMaxB * bp.n },
            reinterpret_cast<bobcat_hard_result_t *>(ro_out_rep.base), kMaxB) == BOBCAT_ERR_UNCORRECTABLE);

        // Fix the 4th error on word 4095 -> now all 4096 words recover bit-identically!
        rx_bad[last * bp.n + 15u] ^= 0x88u;
        std::vector<uint8_t> dec_all(kMaxB * bp.n);
        std::vector<bobcat_hard_result_t> reps_all(kMaxB);
        CHECK(bobcat_rs1b_decode(
            &ctx, &bp, kMaxB,
            { rx_bad.data(), rx_bad.size() }, { nullptr, 0u },
            { big_ws, bws },
            { dec_all.data(), dec_all.size() },
            reps_all.data(), kMaxB) == BOBCAT_OK);
        CHECK(dec_all == cws);
        for (size_t w = 0u; w < kMaxB; ++w) {
            CHECK(reps_all[w].corrected == 3u);
            CHECK(reps_all[w].kind == BOBCAT_ALGEBRAIC_CORRECTED);
        }
    }


    // -------------------------------------------------------------------------
    // 5. Concurrent Shared-Immutable-Context Thread-Safety Test (TSan-exercised)
    // -------------------------------------------------------------------------
    {
        std::atomic<int> failures{0};
        std::vector<std::thread> workers;
        for (uint32_t tid = 0u; tid < 8u; ++tid) {
            workers.emplace_back([&, tid]() {
                bobcat_rs1b_params_t tp{};
                tp.n = 44u;
                tp.k = 28u;
                tp.polynomial = 0x11Du;
                tp.fcr = 0u;
                tp.prim = 1u;
                tp.basis = BOBCAT_BASIS_POLY;
                tp.soft_mode = BOBCAT_RS_GMD_CHASE;

                size_t tws = 0u;
                if (bobcat_rs1b_workspace_bytes(&tp, 4u, &tws) != BOBCAT_OK) {
                    failures.fetch_add(1);
                    return;
                }
                std::vector<uint8_t> local_ws_vec((tws > 524288u ? tws : 524288u) + 128u);
                uint8_t *lws = reinterpret_cast<uint8_t *>(
                    (reinterpret_cast<uintptr_t>(local_ws_vec.data()) + 63u) & ~uintptr_t{63u});

                for (uint32_t iter = 0u; iter < 64u; ++iter) {
                    uint8_t m4[4 * 28];
                    for (size_t i = 0u; i < sizeof(m4); ++i) {
                        m4[i] = static_cast<uint8_t>((i * 17u + tid * 31u + iter) & 0xFFu);
                    }
                    uint8_t c4[4 * 44] = {};
                    if (bobcat_rs1b_encode(&ctx, &tp, 4u, { m4, sizeof(m4) }, { lws, tws }, { c4, sizeof(c4) }) != BOBCAT_OK) {
                        failures.fetch_add(1);
                        return;
                    }
                    uint8_t rx4[4 * 44];
                    std::memcpy(rx4, c4, sizeof(c4));
                    for (size_t w = 0u; w < 4u; ++w) {
                        rx4[w * 44u + (iter % 44u)] ^= 0xA5u;
                        rx4[w * 44u + ((iter + 13u) % 44u)] ^= 0x5Au;
                    }
                    uint8_t out4[4 * 44] = {};
                    bobcat_hard_result_t rep4[4] = {};
                    if (bobcat_rs1b_decode(&ctx, &tp, 4u, { rx4, sizeof(rx4) }, { nullptr, 0u }, { lws, tws }, { out4, sizeof(out4) }, rep4, 4u) != BOBCAT_OK ||
                        std::memcmp(out4, c4, sizeof(c4)) != 0) {
                        failures.fetch_add(1);
                        return;
                    }

                    bobcat_golay_short_params_t qp{};
                    qp.profile = BOBCAT_SHORT_QR_FORMAT;
                    qp.algorithm = BOBCAT_SHORT_ML;
                    qp.copies = 2u;
                    alignas(64) int16_t qllrs[30];
                    for (uint32_t b = 0u; b < 30u; ++b) {
                        qllrs[b] = (((0x5412u >> (14u - (b % 15u))) & 1u) == 0u) ? 2048 : -2048;
                    }
                    bobcat_rx_t qrx{};
                    qrx.policy = &pol;
                    qrx.data = { qllrs, 30u, 16u };
                    uint8_t qv = 99u;
                    bobcat_soft_result_t qrep{};
                    if (bobcat_golay_short_decode_soft(&ctx, &qp, &qrx, { lws, 524288u }, { &qv, 1u }, &qrep) != BOBCAT_OK || qv != 0u) {
                        failures.fetch_add(1);
                        return;
                    }
                }
            });
        }
        for (auto &th : workers) {
            th.join();
        }
        CHECK(failures.load() == 0);
    }

    std::printf("test_rs1b_kat: PASS (6 Section-3.2 smoke vectors, QR Format/Version 66 codewords, 155/125 glare, B=4096 PROT_READ atomicity)\n");
    return 0;
}
