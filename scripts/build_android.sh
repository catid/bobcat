#!/usr/bin/env bash
# Bobcat (BOBCAT_1.0) — Android NDK Cross-Build & 16 KiB ELF Page-Size Verifier
# Builds arm64-v8a, armeabi-v7a, x86_64 and verifies LOAD p_align >= 0x4000.
# SPDX-License-Identifier: BSD-3-Clause

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

NDK_ROOT="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-${ANDROID_NDK:-}}}"
if [[ -z "${NDK_ROOT}" && -d "${HOME}/Android/Sdk/ndk" ]]; then
    NDK_ROOT="$(find "${HOME}/Android/Sdk/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -n 1)"
fi
if [[ -z "${NDK_ROOT}" || ! -f "${NDK_ROOT}/build/cmake/android.toolchain.cmake" ]]; then
    echo "ERROR: Android NDK not found. Set ANDROID_NDK_HOME to your NDK directory." >&2
    exit 1
fi

BUILD_ROOT="${BUILD_ROOT:-${REPO_ROOT}/build-android}"
ANDROID_API="${ANDROID_API:-24}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
BUILD_TESTS="${BUILD_TESTS:-OFF}"
ABIS="${ABIS:-arm64-v8a armeabi-v7a x86_64}"
JOBS="${JOBS:-3}"

READELF_BIN=""
for cand in \
    "${NDK_ROOT}"/toolchains/llvm/prebuilt/*/bin/llvm-readelf \
    "$(command -v llvm-readelf 2>/dev/null || true)" \
    "$(command -v readelf 2>/dev/null || true)"; do
    if [[ -n "${cand}" && -x "${cand}" ]]; then
        READELF_BIN="${cand}"
        break
    fi
done
if [[ -z "${READELF_BIN}" ]]; then
    echo "ERROR: Neither llvm-readelf nor readelf found to verify 16 KiB LOAD alignment." >&2
    exit 1
fi

for abi in ${ABIS}; do
    bdir="${BUILD_ROOT}/${abi}"
    echo "=== Configuring Bobcat for Android ABI=${abi} (android-${ANDROID_API}) ==="
    cmake -S "${REPO_ROOT}" -B "${bdir}" \
        -DCMAKE_TOOLCHAIN_FILE="${NDK_ROOT}/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="${abi}" \
        -DANDROID_PLATFORM="android-${ANDROID_API}" \
        -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
        -DBOBCAT_ANDROID_16K_PAGES=ON \
        -DBOBCAT_BUILD_SHARED=ON \
        -DBOBCAT_BUILD_TESTS="${BUILD_TESTS}" \
        -DBOBCAT_BUILD_BENCH=OFF \
        -DBOBCAT_ENABLE_PGO=OFF \
        -DBOBCAT_TEST_HOOKS=OFF
    cmake --build "${bdir}" -j "${JOBS}"

    so_path="${bdir}/libbobcat.so"
    if [[ ! -f "${so_path}" ]]; then
        echo "ERROR: Expected shared library ${so_path} was not produced." >&2
        exit 1
    fi

    python3 -B - "${READELF_BIN}" "${so_path}" "${abi}" << 'PYCHK'
import re
import subprocess
import sys

readelf_bin, so_path, abi = sys.argv[1], sys.argv[2], sys.argv[3]
out = subprocess.check_output([readelf_bin, "-l", "-W", so_path], text=True)
aligns = []
for line in out.splitlines():
    s = line.strip()
    if s.startswith("LOAD"):
        toks = s.split()
        align_tok = toks[-1]
        if align_tok.startswith("0x") or align_tok.startswith("0X"):
            aligns.append(int(align_tok, 16))
if not aligns:
    print(f"ERROR: No LOAD segments parsed in {so_path}", file=sys.stderr)
    sys.exit(1)
min_align = min(aligns)
if min_align < 0x4000:
    print(f"ERROR: {abi} {so_path} has LOAD alignment {hex(min_align)} < 0x4000 (16 KiB)!", file=sys.stderr)
    sys.exit(1)
print(f"PASS: {abi} {so_path} LOAD alignments={[hex(a) for a in aligns]} (>= 0x4000)")
PYCHK
done

echo "PASS: All Android ABIs (${ABIS}) built and passed 16 KiB LOAD segment alignment."
