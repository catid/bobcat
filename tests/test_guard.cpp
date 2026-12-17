/*
 * Bobcat (BOBCAT_1.0) — Hardware mprotect(PROT_READ) VTC write-trap & guard-page test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/commit.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

int main() {
    const size_t page_sz = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    void *ro_page = mmap(nullptr, page_sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(ro_page != MAP_FAILED);
    memset(ro_page, 0xD3, page_sz);
    /* Lock page strictly read-only: ANY single-byte speculative store triggers SIGSEGV! */
    CHECK(mprotect(ro_page, page_sz, PROT_READ) == 0);

    bobcat_context_t ctx{};
    bobcat_verify_policy_t pol{};
    CHECK(bobcat_context_init(&ctx, sizeof(ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(bobcat_verify_policy_init(&pol, sizeof(pol)) == BOBCAT_OK);

    alignas(64) uint8_t ws[1024];
    int16_t samples[8] = { 100, -100, 200, -200, 300, -300, 400, -400 };

    /* 1. Failing bobcat_context_init & bobcat_verify_policy_init pointing at PROT_READ page */
    CHECK(bobcat_context_init(static_cast<bobcat_context_t *>(ro_page), 16u, BOBCAT_ISA_AUTO, 0u) == BOBCAT_ERR_BUFFER_TOO_SMALL);
    CHECK(bobcat_context_init(static_cast<bobcat_context_t *>(ro_page), 32u, BOBCAT_ISA_AUTO, 0x8000u) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_verify_policy_init(static_cast<bobcat_verify_policy_t *>(ro_page), 32u) == BOBCAT_ERR_BUFFER_TOO_SMALL);
    CHECK(bobcat_verify_workspace_bytes(0u, static_cast<size_t *>(ro_page)) == BOBCAT_ERR_INVALID_ARG);
    CHECK(bobcat_verify_workspace_bytes(65u, static_cast<size_t *>(ro_page)) == BOBCAT_ERR_INVALID_ARG);

    /* 2. Failing bobcat_quantize pointing output llrs at PROT_READ page */
    CHECK(bobcat_quantize(&ctx, &pol, { samples, sizeof(samples) }, 16u, { ro_page, 8u }) == BOBCAT_ERR_BUFFER_TOO_SMALL);
    CHECK(bobcat_quantize(&ctx, &pol, { samples, sizeof(samples) }, 12u, { ro_page, 64u }) == BOBCAT_ERR_INVALID_ARG);

    /* 3. Failing bobcat_verify pointing out at PROT_READ page */
    bobcat_candidate_t bad_cand = { 100, 50, 0u, BOBCAT_CHECK_REENCODE, 0u, 0u }; /* lo > hi */
    bobcat_evidence_t ev = { sizeof(ev), BOBCAT_ABI_VERSION, BOBCAT_V_COMPLETE, 0u, BOBCAT_LOG_ZERO, 1310720 };
    CHECK(bobcat_verify(&ctx, &pol, &ev, &bad_cand, 1u, { ws, 384u },
                        static_cast<bobcat_verify_result_t *>(ro_page)) == BOBCAT_ERR_INVALID_ARG);
    /* Unaligned workspace (1..63 offsets) must fail before touching PROT_READ out */
    bad_cand.log_mass_hi = 100;
    for (size_t off = 1u; off < 64u; ++off) {
        CHECK(bobcat_verify(&ctx, &pol, &ev, &bad_cand, 1u, { ws + off, 384u },
                            static_cast<bobcat_verify_result_t *>(ro_page)) == BOBCAT_ERR_UNALIGNED_WORKSPACE);
    }
    /* One-byte-short workspace (319 vs 320 for L=1) must fail without touching PROT_READ out */
    CHECK(bobcat_verify(&ctx, &pol, &ev, &bad_cand, 1u, { ws, 319u },
                        static_cast<bobcat_verify_result_t *>(ro_page)) == BOBCAT_ERR_WORKSPACE_TOO_SMALL);

    /* 4. Single-use VerifiedTicket rejection pointing payload & report at PROT_READ page */
    bobcat::VerifiedTicket ticket{};
    bobcat_verify_result_t unacc{};
    unacc.log_post_ratio = 1310720;
    unacc.accepted = 0u;
    unacc.candidate_count = 1u;
    unacc.flags = 63u;
    unacc.winner = 0u;
    CHECK(!bobcat::VerifiedTicket::issue(&ticket, samples, sizeof(samples), 1u, 1u, unacc));

    bobcat_result_t dummy_rep{};
    dummy_rep.verify = unacc;
    CHECK(ticket.commit_soft({ ro_page, 64u }, samples, sizeof(samples), 1u, 1u, dummy_rep,
                             static_cast<bobcat_result_t *>(ro_page)) == BOBCAT_ERR_INTERNAL);

    CHECK(munmap(ro_page, page_sz) == 0);
    printf("PASS: test_guard (0 speculative stores verified via hardware PROT_READ pages)\n");
    return 0;
}
