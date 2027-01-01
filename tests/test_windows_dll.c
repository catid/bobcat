/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bobcat/bobcat.h>
#include <bobcat/soft_decision.h>

/* Link both import libraries and require the actual CMake output names.
 * A stale DLL on PATH must not conceal an import-name mismatch. */
int main(int argc, char **argv) {
    if (argc != 3 || !GetModuleHandleA(argv[1]) || !GetModuleHandleA(argv[2]))
        return 1;
    return bobcat_abi_version() != BOBCAT_ABI_VERSION ||
           bobcat_sd_abi_version() != BOBCAT_ABI_VERSION;
}
