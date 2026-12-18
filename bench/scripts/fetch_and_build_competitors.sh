#!/usr/bin/env bash
# Bobcat (BOBCAT_1.0) — Out-of-Tree License-Isolated Competitor Fetch & Build Script
# Copyright (c) 2026 Christopher A. Taylor.  All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#
# Clones, verifies exact 40-hex commit SHAs, and compiles all 10 OSS competitor
# repositories plus process-isolated CLI benchmark adapters strictly outside the
# Bobcat source tree (default: /tmp/bobcat_competitors) so zero third-party or
# copyleft (LGPL-2.1 / GPL-2.0) code is ever vendored or linked into libbobcat.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
SANDBOX="${BOBCAT_COMPETITORS_DIR:-/tmp/bobcat_competitors}"
SKIP_BOBCAT=0
EXPLICIT_LIBBOBCAT=""
EXPLICIT_BOBCAT_BUILD_DIR=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --sandbox|--competitors-dir)
      SANDBOX="$2"
      shift 2
      ;;
    --skip-bobcat)
      SKIP_BOBCAT=1
      shift
      ;;
    --libbobcat)
      EXPLICIT_LIBBOBCAT="$2"
      SKIP_BOBCAT=1
      shift 2
      ;;
    --bobcat-build-dir)
      EXPLICIT_BOBCAT_BUILD_DIR="$2"
      SKIP_BOBCAT=1
      shift 2
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

DEPS="${SANDBOX}/deps"
BUILD="${SANDBOX}/build"
OBJ="${BUILD}/obj"
BIN="${SANDBOX}/bin"
VEC="${SANDBOX}/vectors"
BOBCAT_BUILD="${EXPLICIT_BOBCAT_BUILD_DIR:-${SANDBOX}/build_bobcat}"
TARGET_LIBBOBCAT="${EXPLICIT_LIBBOBCAT:-${BOBCAT_BUILD}/libbobcat.so}"

mkdir -p "${DEPS}" "${BUILD}" "${OBJ}" "${BIN}" "${VEC}"

if [[ -z "${CC:-}" ]]; then
  if command -v gcc-13 >/dev/null 2>&1; then CC="gcc-13"; else CC="gcc"; fi
fi
if [[ -z "${CXX:-}" ]]; then
  if command -v g++-13 >/dev/null 2>&1; then CXX="g++-13"; else CXX="g++"; fi
fi
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 8)}"
OPT_FLAGS="-O3 -DNDEBUG -march=native"

echo "[bobcat-oss] Sandbox: ${SANDBOX} (CC=${CC}, CXX=${CXX}, JOBS=${JOBS})"

# Exact pinned 40-hex commit SHAs
SHA_AFF3CT="89800611e46bbc6b91472b4beb80da558fa90379"
SHA_AFF3CT_MIPP_SUBMODULE="9582f844b2b111829d3aa52f97ebd1efcec66ac7"
SHA_KA9Q="8b843ea04acc26d159ef052da812290877ba8479"
SHA_LIBCORRECT="ee82e6673a806dfdf0a969b975ab36596ecc5401"
SHA_FT8_LIB="9fec6ca39886edbf96f4f5e71edc76da5074e871"
SHA_CODEC2="e04e2e5a5a2667c526904d8a29b6942f26e03f86"
SHA_LIBM17="c749bb409c624baf3c189156c1c930630e981db1"
SHA_ZXING="e6498184238c94bb3b1a2bb84b564315148b47d5"
SHA_QUIRC="92ebeb5430247769c13c7836e6855fd75b75c850"
SHA_LIBDMTX="55720382c55ebe0f6d5a2dacb31ab0faa94c1acc"
SHA_DUMP1090="465e06330372ab0586a6a5063c66b60a8750f2b6"

fetch_pinned() {
  local name="$1"
  local url="$2"
  local sha="$3"
  local with_submodules="${4:-0}"
  local dst="${DEPS}/${name}"

  if [[ -d "${dst}/.git" ]] && [[ "$(git -C "${dst}" rev-parse HEAD 2>/dev/null || true)" == "${sha}" ]]; then
    echo "[cached] ${name} @ ${sha}"
  else
    echo "[fetch]  ${name} (${url} @ ${sha})"
    rm -rf "${dst}"
    mkdir -p "${dst}"
    git -C "${dst}" init -q
    git -C "${dst}" remote add origin "${url}"
    if ! git -C "${dst}" fetch -q --depth 1 origin "${sha}"; then
      git -C "${dst}" fetch -q origin
    fi
    git -C "${dst}" checkout -q "${sha}"
  fi

  local actual
  actual="$(git -C "${dst}" rev-parse HEAD)"
  if [[ "${actual}" != "${sha}" ]]; then
    echo "ERROR: SHA mismatch for ${name}: expected ${sha}, got ${actual}" >&2
    exit 1
  fi

  if [[ "${with_submodules}" == "1" ]]; then
    if [[ ! -f "${dst}/lib/MIPP/include/mipp.h" ]]; then
      git -C "${dst}" submodule update --init --recursive --force
    fi
    local mipp_actual
    mipp_actual="$(git -C "${dst}/lib/MIPP" rev-parse HEAD)"
    if [[ "${mipp_actual}" != "${SHA_AFF3CT_MIPP_SUBMODULE}" ]]; then
      git -C "${dst}" submodule update --init --recursive --force
      mipp_actual="$(git -C "${dst}/lib/MIPP" rev-parse HEAD)"
    fi
    if [[ "${mipp_actual}" != "${SHA_AFF3CT_MIPP_SUBMODULE}" ]]; then
      echo "ERROR: aff3ct MIPP submodule SHA mismatch: expected ${SHA_AFF3CT_MIPP_SUBMODULE}, got ${mipp_actual}" >&2
      exit 1
    fi
  fi
}

fetch_pinned "aff3ct"     "https://github.com/aff3ct/aff3ct.git"             "${SHA_AFF3CT}" 1
fetch_pinned "ka9q-fec"   "https://github.com/Opendigitalradio/ka9q-fec.git" "${SHA_KA9Q}"
fetch_pinned "libcorrect" "https://github.com/quiet/libcorrect.git"          "${SHA_LIBCORRECT}"
fetch_pinned "ft8_lib"    "https://github.com/kgoba/ft8_lib.git"             "${SHA_FT8_LIB}"
fetch_pinned "codec2"     "https://github.com/drowe67/codec2.git"            "${SHA_CODEC2}"
fetch_pinned "libm17"     "https://github.com/M17-Project/libm17.git"        "${SHA_LIBM17}"
fetch_pinned "zxing-cpp"  "https://github.com/zxing-cpp/zxing-cpp.git"       "${SHA_ZXING}"
fetch_pinned "quirc"      "https://github.com/dlbeer/quirc.git"              "${SHA_QUIRC}"
fetch_pinned "libdmtx"    "https://github.com/dmtx/libdmtx.git"              "${SHA_LIBDMTX}"
fetch_pinned "dump1090"   "https://github.com/flightaware/dump1090.git"      "${SHA_DUMP1090}"

# R3-P1-05 + R4-P1-03: Invalidate cached archive/object builds whenever dependency git SHA, compiler/flags,
# OR the on-disk archive/object SHA-256 digest changes (so replaced archives are never reused)!
hash_artifact_file() {
  sha256sum "$1" | awk '{print $1}'
}

needs_dep_rebuild() {
  local dep_id="$1"
  local dep_sha="$2"
  local artifact="$3"
  local clean_target="$4"
  local extra_artifact="${5:-}"
  local stamp_file="${BUILD}/.${dep_id}.stamp"
  if [[ -f "${artifact}" && -f "${stamp_file}" ]]; then
    local art_sha
    art_sha="$(hash_artifact_file "${artifact}")"
    local expected="${dep_sha}|${CC}|${CXX}|${OPT_FLAGS}|${art_sha}"
    if [[ -n "${extra_artifact}" ]]; then
      if [[ ! -f "${extra_artifact}" ]]; then
        rm -rf "${clean_target}" "${artifact}" "${extra_artifact}" "${stamp_file}"
        return 0
      fi
      expected="${expected}|$(hash_artifact_file "${extra_artifact}")"
    fi
    if [[ "$(cat "${stamp_file}")" == "${expected}" ]]; then
      return 1
    fi
  fi
  rm -rf "${clean_target}" "${artifact}" "${stamp_file}"
  return 0
}

write_dep_stamp() {
  local dep_id="$1"
  local dep_sha="$2"
  local artifact="$3"
  local extra_artifact="${4:-}"
  local art_sha
  art_sha="$(hash_artifact_file "${artifact}")"
  local val="${dep_sha}|${CC}|${CXX}|${OPT_FLAGS}|${art_sha}"
  if [[ -n "${extra_artifact}" ]]; then
    val="${val}|$(hash_artifact_file "${extra_artifact}")"
  fi
  printf '%s' "${val}" > "${BUILD}/.${dep_id}.stamp"
}

# 1. aff3ct static library (MIT)
if needs_dep_rebuild "aff3ct" "${SHA_AFF3CT}" "${BUILD}/aff3ct/lib/libaff3ct-3.0.2.a" "${BUILD}/aff3ct" "${BUILD}/aff3ct/lib/streampu/lib/cpptrace/lib/libcpptrace.a"; then
  echo "[build] aff3ct"
  cmake -S "${DEPS}/aff3ct" -B "${BUILD}/aff3ct" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_CXX_COMPILER="${CXX}" \
    -DAFF3CT_OVERRIDE_VERSION="3.0.2" \
    -DAFF3CT_COMPILE_EXE=OFF \
    -DAFF3CT_COMPILE_STATIC_LIB=ON \
    -DAFF3CT_COMPILE_SHARED_LIB=OFF \
    -DCMAKE_CXX_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_CXX_FLAGS_RELEASE="${OPT_FLAGS}"
  cmake --build "${BUILD}/aff3ct" -j "${JOBS}"
  write_dep_stamp "aff3ct" "${SHA_AFF3CT}" "${BUILD}/aff3ct/lib/libaff3ct-3.0.2.a" "${BUILD}/aff3ct/lib/streampu/lib/cpptrace/lib/libcpptrace.a"
fi

# 2. ka9q-fec shared library (LGPL-2.1+)
if needs_dep_rebuild "ka9q" "${SHA_KA9Q}" "${BUILD}/ka9q/libfec.so" "${BUILD}/ka9q"; then
  echo "[build] ka9q-fec"
  cmake -S "${DEPS}/ka9q-fec" -B "${BUILD}/ka9q" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_C_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_C_FLAGS_RELEASE="${OPT_FLAGS}"
  cmake --build "${BUILD}/ka9q" -j "${JOBS}"
  write_dep_stamp "ka9q" "${SHA_KA9Q}" "${BUILD}/ka9q/libfec.so"
fi

# 3. libcorrect static library (BSD-3-Clause)
if needs_dep_rebuild "libcorrect" "${SHA_LIBCORRECT}" "${BUILD}/libcorrect/lib/libcorrect.a" "${BUILD}/libcorrect"; then
  echo "[build] libcorrect"
  cmake -S "${DEPS}/libcorrect" -B "${BUILD}/libcorrect" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_C_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_C_FLAGS_RELEASE="${OPT_FLAGS}"
  cmake --build "${BUILD}/libcorrect" -j "${JOBS}"
  write_dep_stamp "libcorrect" "${SHA_LIBCORRECT}" "${BUILD}/libcorrect/lib/libcorrect.a"
fi

# 4. ft8_lib standalone LDPC + CRC-14 archive (MIT)
if needs_dep_rebuild "ft8_lib" "${SHA_FT8_LIB}" "${BUILD}/libft8_core.a" "${OBJ}/ft8"; then
  echo "[build] ft8_lib"
  mkdir -p "${OBJ}/ft8"
  "${CC}" ${OPT_FLAGS} -I"${DEPS}/ft8_lib" -c "${DEPS}/ft8_lib/ft8/ldpc.c"      -o "${OBJ}/ft8/ldpc.o"
  "${CC}" ${OPT_FLAGS} -I"${DEPS}/ft8_lib" -c "${DEPS}/ft8_lib/ft8/constants.c" -o "${OBJ}/ft8/constants.o"
  "${CC}" ${OPT_FLAGS} -I"${DEPS}/ft8_lib" -c "${DEPS}/ft8_lib/ft8/crc.c"       -o "${OBJ}/ft8/crc.o"
  ar rcs "${BUILD}/libft8_core.a" "${OBJ}/ft8/ldpc.o" "${OBJ}/ft8/constants.o" "${OBJ}/ft8/crc.o"
  write_dep_stamp "ft8_lib" "${SHA_FT8_LIB}" "${BUILD}/libft8_core.a"
fi

# 5. codec2 standalone LDPC archive (LGPL-2.1, zero audio/speex deps)
if needs_dep_rebuild "codec2" "${SHA_CODEC2}" "${BUILD}/libcodec2_ldpc.a" "${OBJ}/codec2"; then
  echo "[build] codec2 standalone LDPC"
  mkdir -p "${OBJ}/codec2"
  for src_file in \
      mpdecode_core.c ldpc_codes.c phi0.c interldpc.c \
      H_128_256_5.c HRA_112_112.c HRA_56_56.c H_256_512_4.c \
      H_1024_2048_4f.c H_4096_8192_3d.c; do
    "${CC}" ${OPT_FLAGS} -ffunction-sections -fdata-sections \
      -I"${DEPS}/codec2/src" \
      -c "${DEPS}/codec2/src/${src_file}" \
      -o "${OBJ}/codec2/${src_file%.c}.o"
  done
  ar rcs "${BUILD}/libcodec2_ldpc.a" "${OBJ}/codec2/"*.o
  write_dep_stamp "codec2" "${SHA_CODEC2}" "${BUILD}/libcodec2_ldpc.a"
fi

# 6. libm17 static library (GPL-2.0 — strictly process-isolated CLI)
if needs_dep_rebuild "libm17" "${SHA_LIBM17}" "${BUILD}/libm17/libm17.a" "${BUILD}/libm17"; then
  echo "[build] libm17"
  cmake -S "${DEPS}/libm17" -B "${BUILD}/libm17" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_TESTING=OFF \
    -DCMAKE_C_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_C_FLAGS_RELEASE="${OPT_FLAGS}"
  cmake --build "${BUILD}/libm17" -j "${JOBS}"
  write_dep_stamp "libm17" "${SHA_LIBM17}" "${BUILD}/libm17/libm17.a"
fi

# 7. zxing-cpp core library (Apache-2.0)
if needs_dep_rebuild "zxing" "${SHA_ZXING}" "${BUILD}/zxing/core/libZXing.a" "${BUILD}/zxing"; then
  echo "[build] zxing-cpp"
  cmake -S "${DEPS}/zxing-cpp" -B "${BUILD}/zxing" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_CXX_COMPILER="${CXX}" \
    -DBUILD_SHARED_LIBS=OFF \
    -DZXING_WRITERS=OFF \
    -DZXING_EXAMPLES=OFF \
    -DZXING_BLACKBOX_TESTS=OFF \
    -DZXING_UNIT_TESTS=OFF \
    -DCMAKE_CXX_FLAGS="${OPT_FLAGS}" \
    -DCMAKE_CXX_FLAGS_RELEASE="${OPT_FLAGS}"
  cmake --build "${BUILD}/zxing" -j "${JOBS}"
  write_dep_stamp "zxing" "${SHA_ZXING}" "${BUILD}/zxing/core/libZXing.a"
fi

# 8. quirc static library (ISC)
if needs_dep_rebuild "quirc" "${SHA_QUIRC}" "${BUILD}/libquirc.a" "${OBJ}/quirc"; then
  echo "[build] quirc"
  mkdir -p "${OBJ}/quirc"
  for src_file in decode.c identify.c quirc.c version_db.c; do
    "${CC}" ${OPT_FLAGS} -I"${DEPS}/quirc/lib" \
      -c "${DEPS}/quirc/lib/${src_file}" \
      -o "${OBJ}/quirc/${src_file%.c}.o"
  done
  ar rcs "${BUILD}/libquirc.a" "${OBJ}/quirc/"*.o
  write_dep_stamp "quirc" "${SHA_QUIRC}" "${BUILD}/libquirc.a"
fi

# 9. libdmtx single-TU object (BSD-2-Clause)
if needs_dep_rebuild "libdmtx" "${SHA_LIBDMTX}" "${OBJ}/dmtx.o" "${OBJ}/dmtx.o"; then
  echo "[build] libdmtx"
  "${CC}" ${OPT_FLAGS} -DVERSION='"0.7.7"' -I"${DEPS}/libdmtx" \
    -c "${DEPS}/libdmtx/dmtx.c" -o "${OBJ}/dmtx.o"
  write_dep_stamp "libdmtx" "${SHA_LIBDMTX}" "${OBJ}/dmtx.o"
fi

# 10. dump1090 Mode-S / ADS-B CRC-24 object (GPL-2.0+ — strictly process-isolated CLI)
if needs_dep_rebuild "dump1090" "${SHA_DUMP1090}" "${OBJ}/dump1090_crc.o" "${OBJ}/dump1090_crc.o"; then
  echo "[build] dump1090 crc.o"
  "${CC}" ${OPT_FLAGS} -I"${DEPS}/dump1090" \
    -c "${DEPS}/dump1090/crc.c" -o "${OBJ}/dump1090_crc.o"
  write_dep_stamp "dump1090" "${SHA_DUMP1090}" "${OBJ}/dump1090_crc.o"
fi

# 11. Out-of-tree Release build of libbobcat.so (optional --skip-bobcat when using --bobcat-build-dir)
if [[ "${SKIP_BOBCAT}" -eq 0 ]]; then
  echo "[build] libbobcat.so (${BOBCAT_BUILD})"
  cmake -S "${REPO_ROOT}" -B "${BOBCAT_BUILD}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_CXX_COMPILER="${CXX}" \
    -DBUILD_SHARED_LIBS=ON \
    -DBOBCAT_TEST_HOOKS=OFF \
    -DBOBCAT_BUILD_TESTS=OFF \
    -DBOBCAT_BUILD_BENCH=OFF
  cmake --build "${BOBCAT_BUILD}" -j "${JOBS}"
fi

# 12. Compile all 11 BSD-3-Clause CLI benchmark adapter binaries into ${BIN}/
echo "[build] Compiling CLI benchmark adapters -> ${BIN}"
ADAPTER_DIR="${REPO_ROOT}/bench/competitors"

"${CXX}" -std=c++20 ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${REPO_ROOT}/include" \
  "${ADAPTER_DIR}/adapter_bobcat.cpp" -ldl \
  -o "${BIN}/bobcat-bench-bobcat"

"${CXX}" -std=c++17 ${OPT_FLAGS} -fopenmp \
  -ffunction-sections -fdata-sections \
  -DAFF3CT_EXT_STRINGS -DAFF3CT_MULTI_PREC -DSPU_COLORS -DSPU_STACKTRACE -DMIPP_ENABLE_BACKTRACE \
  -DCPPTRACE_STATIC_DEFINE \
  -I"${ADAPTER_DIR}" -I"${REPO_ROOT}/src" \
  -I"${DEPS}/aff3ct/include" \
  -I"${DEPS}/aff3ct/lib/MIPP/include" \
  -I"${DEPS}/aff3ct/lib/streampu/include" \
  -I"${DEPS}/aff3ct/lib/streampu/lib/rang/include" \
  -I"${DEPS}/aff3ct/lib/streampu/lib/json/include" \
  -I"${DEPS}/aff3ct/lib/streampu/lib/cpptrace/include" \
  -I"${BUILD}/aff3ct/lib/streampu/lib/cpptrace/include" \
  -I"${DEPS}/aff3ct/lib/cli/src" \
  -I"${DEPS}/aff3ct/lib/date/include/date" \
  "${ADAPTER_DIR}/adapter_aff3ct.cpp" \
  "${BUILD}/aff3ct/lib/libaff3ct-3.0.2.a" \
  "${BUILD}/aff3ct/lib/streampu/lib/cpptrace/lib/libcpptrace.a" \
  -Wl,--gc-sections -ldl -lpthread \
  -o "${BIN}/bobcat-bench-aff3ct"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/ka9q-fec" \
  "${ADAPTER_DIR}/adapter_ka9q.c" \
  -L"${BUILD}/ka9q" -Wl,-rpath,"${BUILD}/ka9q" -lfec -lm \
  -o "${BIN}/bobcat-bench-ka9q"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/libcorrect/include" \
  "${ADAPTER_DIR}/adapter_libcorrect.c" \
  "${BUILD}/libcorrect/lib/libcorrect.a" -lm \
  -o "${BIN}/bobcat-bench-libcorrect"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/ft8_lib" \
  "${ADAPTER_DIR}/adapter_ft8_lib.c" \
  "${BUILD}/libft8_core.a" -lm \
  -o "${BIN}/bobcat-bench-ft8-lib"

"${CC}" ${OPT_FLAGS} -ffunction-sections -fdata-sections \
  -I"${ADAPTER_DIR}" -I"${DEPS}/codec2/src" \
  "${ADAPTER_DIR}/adapter_codec2.c" \
  "${BUILD}/libcodec2_ldpc.a" \
  -Wl,--gc-sections -lm \
  -o "${BIN}/bobcat-bench-codec2"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/libm17" \
  "${ADAPTER_DIR}/adapter_libm17.c" \
  "${BUILD}/libm17/libm17.a" -lm \
  -o "${BIN}/bobcat-bench-libm17"

"${CXX}" -std=c++20 ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/zxing-cpp/core/src" \
  "${ADAPTER_DIR}/adapter_zxing.cpp" \
  "${BUILD}/zxing/core/libZXing.a" -lpthread \
  -o "${BIN}/bobcat-bench-zxing"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/quirc/lib" \
  "${ADAPTER_DIR}/adapter_quirc.c" \
  "${BUILD}/libquirc.a" -lm \
  -o "${BIN}/bobcat-bench-quirc"

"${CC}" ${OPT_FLAGS} -DVERSION='"0.7.7"' \
  -I"${ADAPTER_DIR}" -I"${DEPS}/libdmtx" \
  "${ADAPTER_DIR}/adapter_libdmtx.c" \
  -lm \
  -o "${BIN}/bobcat-bench-libdmtx"

"${CC}" ${OPT_FLAGS} \
  -I"${ADAPTER_DIR}" -I"${DEPS}/dump1090" \
  "${ADAPTER_DIR}/adapter_dump1090.c" \
  "${OBJ}/dump1090_crc.o" -lm \
  -o "${BIN}/bobcat-bench-dump1090"

# 13. Emit build-time binary provenance manifest binding each compiled adapter SHA-256 & libbobcat.so to its exact checkout SHA (R2-P1-08 + R4-P1-03)
python3 -B - "${SANDBOX}" "${CC}" "${CXX}" "${OPT_FLAGS}" "${TARGET_LIBBOBCAT}" "${REPO_ROOT}" << 'PY'
import hashlib, json, subprocess, sys
from pathlib import Path

comp_dir = Path(sys.argv[1]).resolve()
cc_bin, cxx_bin, opt_flags = sys.argv[2], sys.argv[3], sys.argv[4]
target_libbobcat = Path(sys.argv[5]).resolve()
repo_root = Path(sys.argv[6]).resolve()
bin_dir = comp_dir / "bin"
deps_dir = comp_dir / "deps"

ADAPTER_REPOS = {
    "bobcat-bench-aff3ct":     ("aff3ct",     "build/aff3ct/lib/libaff3ct-3.0.2.a"),
    "bobcat-bench-ka9q":       ("ka9q-fec",   "build/ka9q/libfec.so"),
    "bobcat-bench-libcorrect": ("libcorrect", "build/libcorrect/lib/libcorrect.a"),
    "bobcat-bench-ft8-lib":    ("ft8_lib",    "build/libft8_core.a"),
    "bobcat-bench-codec2":     ("codec2",     "build/libcodec2_ldpc.a"),
    "bobcat-bench-libm17":     ("libm17",     "build/libm17/libm17.a"),
    "bobcat-bench-zxing":      ("zxing-cpp",  "build/zxing/core/libZXing.a"),
    "bobcat-bench-quirc":      ("quirc",      "build/libquirc.a"),
    "bobcat-bench-libdmtx":    ("libdmtx",    "build/obj/dmtx.o"),
    "bobcat-bench-dump1090":   ("dump1090",   "build/obj/dump1090_crc.o"),
}

adapters = {}
for bname, (rname, lib_rel) in sorted(ADAPTER_REPOS.items()):
    bpath = bin_dir / bname
    rpath = deps_dir / rname
    lpath = comp_dir / lib_rel
    if not bpath.is_file():
        raise SystemExit(f"Missing compiled adapter binary: {bpath}")
    if not lpath.is_file():
        raise SystemExit(f"Missing compiled library/object artifact: {lpath}")
    git_sha = subprocess.check_output(["git", "-C", str(rpath), "rev-parse", "HEAD"], text=True).strip()
    bsha = hashlib.sha256(bpath.read_bytes()).hexdigest()
    lsha = hashlib.sha256(lpath.read_bytes()).hexdigest()
    adapters[bname] = {
        "repo": rname,
        "git_sha": git_sha,
        "bin_sha256": bsha,
        "lib_relpath": lib_rel,
        "lib_sha256": lsha,
    }

ka9q_so = comp_dir / "build/ka9q/libfec.so"
ka9q_so_sha = hashlib.sha256(ka9q_so.read_bytes()).hexdigest()
libbobcat_so = target_libbobcat
if not libbobcat_so.is_file():
    raise SystemExit(
        f"Missing target libbobcat.so at {libbobcat_so}; pass --libbobcat PATH or --bobcat-build-dir DIR (or omit --skip-bobcat)"
    )
libbobcat_so_sha = hashlib.sha256(libbobcat_so.read_bytes()).hexdigest()

def _resolve_bobcat_src_root(lib_path: Path, fallback: Path) -> Path:
    bdir = lib_path.parent.resolve()
    cfile = bdir / "CMakeCache.txt"
    if cfile.is_file():
        for ln in cfile.read_text(errors="replace").splitlines():
            if ln.startswith("CMAKE_HOME_DIRECTORY:INTERNAL="):
                cand = Path(ln.split("=", 1)[1].strip())
                if (cand / "include/bobcat/bobcat.h").is_file():
                    return cand
    if (bdir.parent / "include/bobcat/bobcat.h").is_file():
        return bdir.parent
    return fallback

bobcat_src_root = _resolve_bobcat_src_root(libbobcat_so, repo_root)
bobcat_git_sha = subprocess.check_output(["git", "-C", str(bobcat_src_root), "rev-parse", "HEAD"], text=True).strip()

manifest = {
    "schema_version": 2,
    "cc": cc_bin,
    "cxx": cxx_bin,
    "opt_flags": opt_flags,
    "bobcat_git_sha": bobcat_git_sha,
    "bobcat_adapter_bin_sha256": hashlib.sha256((bin_dir / "bobcat-bench-bobcat").read_bytes()).hexdigest(),
    "libbobcat_so_path": str(libbobcat_so),
    "libbobcat_so_sha256": libbobcat_so_sha,
    "ka9q_libfec_so_sha256": ka9q_so_sha,
    "competitor_adapters": adapters,
}
(comp_dir / "build_manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
print(f"[bobcat-oss] Wrote build_manifest.json ({len(adapters)} bound competitor binaries + shared libraries)")
PY

echo "[bobcat-oss] All 10 competitor libraries + 11 CLI adapters ready in ${BIN}" 
