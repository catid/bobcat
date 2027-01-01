/* SPDX-License-Identifier: BSD-3-Clause */
#include <bobcat/bobcat_ir_harq.h>
#include <stdio.h>
#include <string.h>

static int check_profile(unsigned n, unsigned k) {
    bobcat_ir_plan *plan = NULL;
    uint8_t message[1024], mother[BOBCAT_MAX_N_BITS / 8], guarded[2050];
    if (k + 3 * n > BOBCAT_MAX_BLOCK)
        return bobcat_ir_create(&plan, n, k) != BOBCAT_ERR_INVALID_ARG || plan != NULL;
    if (bobcat_ir_create(&plan, n, k) != BOBCAT_OK) return 1;
    int failed = 0;
    for (unsigned frame = 0; frame < 8 && !failed; ++frame) {
        for (unsigned i = 0; i < k / 8; ++i)
            message[i] = (uint8_t)(37 * i + 61 * frame + 7);
        if (bobcat_encode(k + 3 * n, k, message, mother) != BOBCAT_OK) {
            failed = 1;
            break;
        }
        for (unsigned rv = 1; rv <= 3 && !failed; ++rv) {
            memset(guarded, 0xa5, sizeof guarded);
            if (bobcat_ir_encode(plan, rv, message, guarded + 1) != BOBCAT_OK ||
                guarded[0] != 0xa5 || guarded[1 + n / 8] != 0xa5) {
                failed = 1;
                break;
            }
            for (unsigned j = 0; j < n; ++j) {
                unsigned src = k + 3 * j + rv - 1;
                if (((mother[src / 8] >> (src % 8)) & 1) !=
                    ((guarded[1 + j / 8] >> (j % 8)) & 1)) {
                    fprintf(stderr, "IR packing n=%u k=%u rv=%u bit=%u\n", n, k, rv, j);
                    failed = 1;
                    break;
                }
            }
        }
    }
    bobcat_ir_destroy(plan);
    return failed;
}

int main(void) {
    return check_profile(648, 320) || check_profile(1032, 512) ||
           check_profile(16384, 8192);
}
