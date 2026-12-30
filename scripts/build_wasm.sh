#!/usr/bin/env bash
# Build freestanding zero-import WebAssembly reactor modules for Bobcat 1.0.0:
#   <out_dir>/bobcat_simd128.wasm               (Primary BOBCAT_1.0 18-symbol Bit-FEC, SIMD128)
#   <out_dir>/bobcat_scalar.wasm                (Primary BOBCAT_1.0 18-symbol Bit-FEC, Scalar)
#   <out_dir>/bobcat_soft_decision_simd128.wasm (Companion BOBCAT_SOFT_DECISION_1.0 67-symbol suite, SIMD128)
#   <out_dir>/bobcat_soft_decision_scalar.wasm  (Companion BOBCAT_SOFT_DECISION_1.0 67-symbol suite, Scalar)
#
# Usage: scripts/build_wasm.sh [out_dir]
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/build-wasm}"
mkdir -p "${OUT_DIR}"
OUT_DIR="$(cd "${OUT_DIR}" && pwd)"

if [[ -z "${WASI_SYSROOT:-}" ]]; then
    if [[ -n "${WASI_SDK_PATH:-}" && -d "${WASI_SDK_PATH}/share/wasi-sysroot" ]]; then
        WASI_SYSROOT="${WASI_SDK_PATH}/share/wasi-sysroot"
    elif [[ -d "/opt/wasi-sdk/share/wasi-sysroot" ]]; then
        WASI_SYSROOT="/opt/wasi-sdk/share/wasi-sysroot"
    elif [[ -d "/home/catid/wasm_simd128/carbon_tools/wasi-sysroot" ]]; then
        WASI_SYSROOT="/home/catid/wasm_simd128/carbon_tools/wasi-sysroot"
    elif [[ -d "/usr/share/wasi-sysroot" ]]; then
        WASI_SYSROOT="/usr/share/wasi-sysroot"
    else
        echo "ERROR: WASI_SYSROOT not found (set WASI_SYSROOT or WASI_SDK_PATH)." >&2
        exit 1
    fi
fi

CLANG_BIN="${CC:-}"
CLANGXX_BIN="${CXX:-}"
if [[ -z "${CLANG_BIN}" ]]; then
    for cand in clang-20 clang-19 clang-18 clang; do
        if command -v "${cand}" >/dev/null 2>&1; then CLANG_BIN="${cand}"; break; fi
    done
fi
if [[ -z "${CLANGXX_BIN}" ]]; then
    for cand in clang++-20 clang++-19 clang++-18 clang++; do
        if command -v "${cand}" >/dev/null 2>&1; then CLANGXX_BIN="${cand}"; break; fi
    done
fi

RES_FLAG=""
if [[ -n "${WASI_CLANG_RESOURCE_DIR:-}" && -d "${WASI_CLANG_RESOURCE_DIR}" ]]; then
    RES_FLAG="-resource-dir=${WASI_CLANG_RESOURCE_DIR}"
elif [[ -d "/home/catid/wasm_simd128/carbon_tools/clang-resource" ]]; then
    RES_FLAG="-resource-dir=/home/catid/wasm_simd128/carbon_tools/clang-resource"
fi

JOBS="${JOBS:-8}"

# Freestanding WASI syscall stubs so dlmalloc/libc satisfy wasm-ld with 0 host imports.
STUBS_C="${OUT_DIR}/wasi_freestanding_stubs.c"
STUBS_O="${OUT_DIR}/wasi_freestanding_stubs.o"
trap 'rm -f "${STUBS_C}" "${STUBS_O}"' EXIT

cat > "${STUBS_C}" << 'STUBEOF'
#include <stdint.h>

__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_close(int32_t fd) {
    (void)fd;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_seek(
    int32_t fd, int64_t off, int32_t whence, int32_t newoff_ptr) {
    (void)fd; (void)off; (void)whence; (void)newoff_ptr;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_write(
    int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nwritten_ptr) {
    (void)fd; (void)iovs; (void)iovs_len;
    if (nwritten_ptr) *(uint32_t*)(uintptr_t)nwritten_ptr = 0;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_fd_read(
    int32_t fd, int32_t iovs, int32_t iovs_len, int32_t nread_ptr) {
    (void)fd; (void)iovs; (void)iovs_len;
    if (nread_ptr) *(uint32_t*)(uintptr_t)nread_ptr = 0;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_environ_sizes_get(
    int32_t c_ptr, int32_t b_ptr) {
    if (c_ptr) *(uint32_t*)(uintptr_t)c_ptr = 0;
    if (b_ptr) *(uint32_t*)(uintptr_t)b_ptr = 0;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_environ_get(int32_t e, int32_t b) {
    (void)e; (void)b;
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_clock_time_get(
    int32_t id, int64_t prec, int32_t t_ptr) {
    (void)id; (void)prec;
    if (t_ptr) *(uint64_t*)(uintptr_t)t_ptr = 0;
    return 0;
}
__attribute__((weak)) _Noreturn void __imported_wasi_snapshot_preview1_proc_exit(int32_t code) {
    (void)code;
    __builtin_trap();
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_sched_yield(void) {
    return 0;
}
__attribute__((weak)) int32_t __imported_wasi_snapshot_preview1_poll_oneoff(
    int32_t in_ptr, int32_t out_ptr, int32_t nsubscriptions, int32_t *nevents) {
    (void)in_ptr; (void)out_ptr; (void)nsubscriptions;
    if (nevents) *nevents = 0;
    return 0;
}
STUBEOF

"${CLANG_BIN}" --target=wasm32-wasi --sysroot="${WASI_SYSROOT}" ${RES_FLAG} \
    -O3 -mno-simd128 -mno-relaxed-simd -ffunction-sections -fdata-sections -fno-exceptions \
    -c "${STUBS_C}" -o "${STUBS_O}"

FEC_EXPORT_FLAGS=()
while IFS= read -r sym; do
    sym="$(echo "${sym}" | tr -d '\r[:space:]')"
    if [[ -n "${sym}" ]]; then
        FEC_EXPORT_FLAGS+=("-Wl,--export=${sym}")
    fi
done < "${REPO_ROOT}/abi/exports.txt"
FEC_EXPORT_FLAGS+=("-Wl,--export=malloc" "-Wl,--export=free")

SD_EXPORT_FLAGS=()
while IFS= read -r sym; do
    sym="$(echo "${sym}" | tr -d '\r[:space:]')"
    if [[ -n "${sym}" ]]; then
        SD_EXPORT_FLAGS+=("-Wl,--export=${sym}")
    fi
done < "${REPO_ROOT}/abi/soft_decision_exports.txt"
SD_EXPORT_FLAGS+=("-Wl,--export=malloc" "-Wl,--export=free")

build_one() {
    local variant="$1"
    local simd_opt="$2"
    local bdir="${OUT_DIR}/build_${variant}"
    local out_fec_wasm="${OUT_DIR}/bobcat_${variant}.wasm"
    local out_sd_wasm="${OUT_DIR}/bobcat_soft_decision_${variant}.wasm"

    cmake -S "${REPO_ROOT}" -B "${bdir}" \
        -DCMAKE_TOOLCHAIN_FILE="${REPO_ROOT}/cmake/wasm32.toolchain.cmake" \
        -DWASI_SYSROOT="${WASI_SYSROOT}" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBOBCAT_WASM_SIMD128="${simd_opt}" \
        -DBOBCAT_WASM_RELAXED_SIMD="${BOBCAT_WASM_RELAXED_SIMD:-OFF}" \
        -DBOBCAT_BUILD_SHARED=OFF \
        -DBOBCAT_BUILD_SOFT_DECISION=ON \
        -DBOBCAT_BUILD_TESTS=OFF \
        -DBOBCAT_BUILD_BENCH=OFF \
        -DBOBCAT_ENABLE_PGO=OFF \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

    cmake --build "${bdir}" -j"${JOBS}"

    "${CLANGXX_BIN}" --target=wasm32-wasi --sysroot="${WASI_SYSROOT}" ${RES_FLAG} \
        -O3 -fno-exceptions -fno-rtti -mexec-model=reactor \
        -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all \
        -Wl,--export-table -Wl,--growable-table \
        -Wl,--stack-first -Wl,-z,stack-size=262144 \
        "${FEC_EXPORT_FLAGS[@]}" \
        "${bdir}/libbobcat_static.a" \
        "${STUBS_O}" \
        -o "${out_fec_wasm}"

    local sz_fec
    sz_fec="$(wc -c < "${out_fec_wasm}")"
    echo "[build_wasm] Built ${out_fec_wasm} (${sz_fec} bytes, SIMD128=${simd_opt})"

    "${CLANGXX_BIN}" --target=wasm32-wasi --sysroot="${WASI_SYSROOT}" ${RES_FLAG} \
        -O3 -fno-exceptions -fno-rtti -mexec-model=reactor \
        -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all \
        -Wl,--stack-first -Wl,-z,stack-size=262144 \
        "${SD_EXPORT_FLAGS[@]}" \
        "${bdir}/libbobcat_soft_decision_static.a" \
        "${STUBS_O}" \
        -o "${out_sd_wasm}"

    local sz_sd
    sz_sd="$(wc -c < "${out_sd_wasm}")"
    echo "[build_wasm] Built ${out_sd_wasm} (${sz_sd} bytes, SIMD128=${simd_opt})"
}

build_one simd128 ON
build_one scalar  OFF

if [[ "${BOBCAT_BUILD_SLIM_WASM:-0}" == "1" ]]; then
    for opt_lvl in O3 Oz; do
        bdir="${OUT_DIR}/build_slim_simd128_${opt_lvl}"
        out_slim="${OUT_DIR}/bobcat_slim_zt_simd128_${opt_lvl}.wasm"
        cmake -S "${REPO_ROOT}" -B "${bdir}" \
            -DCMAKE_TOOLCHAIN_FILE="${REPO_ROOT}/cmake/wasm32.toolchain.cmake" \
            -DWASI_SYSROOT="${WASI_SYSROOT}" \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_C_FLAGS_RELEASE="-${opt_lvl} -DNDEBUG" \
            -DCMAKE_CXX_FLAGS_RELEASE="-${opt_lvl} -DNDEBUG" \
            -DBOBCAT_WASM_SIMD128=ON \
            -DBOBCAT_WASM_RELAXED_SIMD="${BOBCAT_WASM_RELAXED_SIMD:-OFF}" \
            -DBOBCAT_SLIM_ZT=ON \
            -DBOBCAT_BUILD_SHARED=OFF \
            -DBOBCAT_BUILD_SOFT_DECISION=OFF \
            -DBOBCAT_BUILD_TESTS=OFF \
            -DBOBCAT_BUILD_BENCH=OFF \
            -DBOBCAT_ENABLE_PGO=OFF \
            -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
        cmake --build "${bdir}" -j"${JOBS}"
        "${CLANGXX_BIN}" --target=wasm32-wasi --sysroot="${WASI_SYSROOT}" ${RES_FLAG} \
            "-${opt_lvl}" -fno-exceptions -fno-rtti -mexec-model=reactor \
            -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all \
            -Wl,--export-table -Wl,--growable-table \
            -Wl,--stack-first -Wl,-z,stack-size=131072 \
            "${FEC_EXPORT_FLAGS[@]}" \
            "${bdir}/libbobcat_static.a" \
            "${STUBS_O}" \
            -o "${out_slim}"
        sz_slim="$(wc -c < "${out_slim}")"
        echo "[build_wasm] Built ${out_slim} (${sz_slim} bytes, SLIM_ZT SIMD128 -${opt_lvl})"
    done
fi
