/*
 * Bobcat (BOBCAT_1.0) — Runtime ISA dispatch & explicit unavailable selector test
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include "core/dispatch.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            abort();                                                           \
        }                                                                      \
    } while (0)

int main() {
    const bobcat_isa_t best = bobcat_detected_isa();
    CHECK(best >= BOBCAT_ISA_SCALAR && best <= BOBCAT_ISA_NEON);
    CHECK(bobcat::is_isa_supported(BOBCAT_ISA_SCALAR));
    CHECK(bobcat::is_isa_supported(best));

    bobcat_context_t auto_ctx{};
    CHECK(bobcat_context_init(&auto_ctx, sizeof(auto_ctx), BOBCAT_ISA_AUTO, 0u) == BOBCAT_OK);
    CHECK(auto_ctx.requested_isa == static_cast<uint32_t>(BOBCAT_ISA_AUTO));
    CHECK(auto_ctx.active_isa == static_cast<uint32_t>(best));

#if defined(__x86_64__) || defined(_M_X64)
    /* NEON must fail with BOBCAT_ERR_UNSUPPORTED_ISA and leave output untouched on x86-64 */
    uint8_t sentinel[sizeof(bobcat_context_t)];
    memset(sentinel, 0xEE, sizeof(sentinel));
    CHECK(bobcat_context_init(reinterpret_cast<bobcat_context_t *>(sentinel),
                              sizeof(sentinel), BOBCAT_ISA_NEON, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xEEu);
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    uint8_t sentinel[sizeof(bobcat_context_t)];
    memset(sentinel, 0xEE, sizeof(sentinel));
    CHECK(bobcat_context_init(reinterpret_cast<bobcat_context_t *>(sentinel),
                              sizeof(sentinel), BOBCAT_ISA_AVX2, 0u) == BOBCAT_ERR_UNSUPPORTED_ISA);
    for (size_t i = 0u; i < sizeof(sentinel); ++i) {
        CHECK(sentinel[i] == 0xEEu);
    }
#endif

    for (int t = static_cast<int>(BOBCAT_ISA_SCALAR); t <= static_cast<int>(BOBCAT_ISA_NEON); ++t) {
        const auto isa = static_cast<bobcat_isa_t>(t);
        bobcat_context_t c{};
        const bobcat_status_t st = bobcat_context_init(&c, sizeof(c), isa, 0u);
        if (bobcat::is_isa_supported(isa)) {
            CHECK(st == BOBCAT_OK);
            CHECK(c.active_isa == static_cast<uint32_t>(isa));
            CHECK(bobcat::resolve_kernel_table(c.active_isa) != nullptr);
        } else {
            CHECK(st == BOBCAT_ERR_UNSUPPORTED_ISA);
        }
    }

    printf("PASS: test_dispatch (best=%s)\n", bobcat_isa_name(best));
    return 0;
}
