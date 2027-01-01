// SPDX-License-Identifier: BSD-3-Clause
#include <bobcat/bobcat.hpp>
#ifdef CONSUME_STANDARDS
#include <bobcat/soft_decision.hpp>
#endif

int main() {
    if (bobcat_abi_version() != BOBCAT_ABI_VERSION) return 1;
#ifdef CONSUME_STANDARDS
    if (bobcat_sd_abi_version() != BOBCAT_ABI_VERSION) return 1;
#endif
    return !bobcat_params_valid(224, 104);
}
