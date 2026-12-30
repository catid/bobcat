#!/usr/bin/env bash
# Stage Bobcat C/C++ headers, sources, ABI manifests, CMake ISA manifest, and LICENSE before `cargo package` / `cargo publish`.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
DEST="${SCRIPT_DIR}/bobcat-sys/_csrc"

rm -rf "${DEST}"
mkdir -p "${DEST}/cmake" "${DEST}/abi"
cp -R "${REPO_ROOT}/include" "${DEST}/include"
cp -R "${REPO_ROOT}/src" "${DEST}/src"
cp -f "${REPO_ROOT}/abi/exports.txt" "${DEST}/abi/exports.txt"
cp -f "${REPO_ROOT}/abi/soft_decision_exports.txt" "${DEST}/abi/soft_decision_exports.txt"
cp -f "${REPO_ROOT}/CMakeLists.txt" "${DEST}/CMakeLists.txt"
cp -f "${REPO_ROOT}/cmake/BobcatISA.cmake" "${DEST}/cmake/BobcatISA.cmake"
cp -f "${REPO_ROOT}/LICENSE" "${SCRIPT_DIR}/bobcat-sys/LICENSE"
cp -f "${REPO_ROOT}/LICENSE" "${SCRIPT_DIR}/bobcat/LICENSE"
echo "Staged Bobcat C/C++ sources, ABI manifests, and LICENSE into ${DEST}"
