#!/usr/bin/env bash
# Bobcat (BOBCAT_1.0) — Build iOS & iOS Simulator Bobcat.xcframework
# Slices: OS64 (arm64), SIMULATORARM64 (arm64), SIMULATOR64 (x86_64)
# SPDX-License-Identifier: BSD-3-Clause

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

BUILD_ROOT="${BUILD_ROOT:-${REPO_ROOT}/build-ios}"
OUTPUT_DIR="${OUTPUT_DIR:-${BUILD_ROOT}/Bobcat.xcframework}"
DEPLOYMENT_TARGET="${DEPLOYMENT_TARGET:-14.0}"
BUILD_TYPE="${BUILD_TYPE:-Release}"

if command -v sysctl >/dev/null 2>&1; then
    DEFAULT_JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
else
    DEFAULT_JOBS="4"
fi
JOBS="${JOBS:-${DEFAULT_JOBS}}"

if ! command -v xcodebuild >/dev/null 2>&1; then
    echo "ERROR: xcodebuild is required on macOS to assemble Bobcat.xcframework." >&2
    exit 1
fi

for slice in OS64 SIMULATORARM64 SIMULATOR64; do
    bdir="${BUILD_ROOT}/${slice}"
    cmake -S "${REPO_ROOT}" -B "${bdir}" \
        -DCMAKE_TOOLCHAIN_FILE="${REPO_ROOT}/cmake/ios.toolchain.cmake" \
        -DPLATFORM="${slice}" \
        -DDEPLOYMENT_TARGET="${DEPLOYMENT_TARGET}" \
        -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
        -DBOBCAT_BUILD_SHARED=OFF \
        -DBOBCAT_BUILD_TESTS=OFF \
        -DBOBCAT_BUILD_BENCH=OFF \
        -DBOBCAT_ENABLE_PGO=OFF \
        -DBOBCAT_TEST_HOOKS=OFF
    cmake --build "${bdir}" --config "${BUILD_TYPE}" -j "${JOBS}"
done

SIM_UNIV_DIR="${BUILD_ROOT}/simulator-universal"
mkdir -p "${SIM_UNIV_DIR}"
lipo -create \
    "${BUILD_ROOT}/SIMULATORARM64/libbobcat_static.a" \
    "${BUILD_ROOT}/SIMULATOR64/libbobcat_static.a" \
    -output "${SIM_UNIV_DIR}/libbobcat_static.a"

rm -rf "${OUTPUT_DIR}"
xcodebuild -create-xcframework \
    -library "${BUILD_ROOT}/OS64/libbobcat_static.a" \
    -headers "${REPO_ROOT}/include" \
    -library "${SIM_UNIV_DIR}/libbobcat_static.a" \
    -headers "${REPO_ROOT}/include" \
    -output "${OUTPUT_DIR}"

echo "Built XCFramework: ${OUTPUT_DIR}"
