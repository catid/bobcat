/*
 * Bobcat (BOBCAT_1.0) — White-box K=7 AVX-512 u16 vs list1 threshold dispatch witness (R3-P1-19)
 * Production libbobcat remains 100% hooks-OFF; this test compiles avx512_common.hpp in an isolated TU.
 * Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "bobcat/bobcat.h"
#include <cstdio>

extern "C" int bobcat_viterbi_k7_witness_run_avx512(void);

int main() {
    bobcat_context_t ctx{};
    if (bobcat_context_init(&ctx, BOBCAT_ISA_AVX512, 0u) != BOBCAT_OK) {
        std::printf("SKIP: test_viterbi_k7_witness (host CPU lacks AVX-512F/BW/VL)\n");
        return 0;
    }
    const int rc = bobcat_viterbi_k7_witness_run_avx512();
    if (rc == 0) {
        std::printf("PASS: test_viterbi_k7_witness (6550->u16, 6551->list1, 65534->list1, delta!=null->listN)\n");
    }
    return rc;
}
