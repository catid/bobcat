#!/usr/bin/env bash
set -euo pipefail

# Build static libbobcat.a via CMake with full per-TU ISA isolation strictly inside bindings/go/native/.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUT_DIR="$SCRIPT_DIR/native"
BUILD_DIR="$OUT_DIR/cmake-build"
JOBS="${BOBCAT_BUILD_JOBS:-12}"

if [ ! -f "$REPO_ROOT/CMakeLists.txt" ] || [ ! -f "$REPO_ROOT/include/bobcat/bobcat.h" ]; then
  echo "error: expected Bobcat CMakeLists.txt and include/bobcat/bobcat.h at $REPO_ROOT" >&2
  exit 1
fi

rm -rf "$BUILD_DIR"
mkdir -p "$OUT_DIR"

GEN_ARGS=()
if [ -n "${CMAKE_GENERATOR:-}" ]; then
  GEN_ARGS=(-G "$CMAKE_GENERATOR")
elif command -v ninja >/dev/null 2>&1; then
  GEN_ARGS=(-G Ninja)
fi

cmake -S "$REPO_ROOT" -B "$BUILD_DIR" ${GEN_ARGS[@]+"${GEN_ARGS[@]}"} \
  -DCMAKE_BUILD_TYPE=Release \
  -DBOBCAT_BUILD_SHARED=OFF \
  -DBOBCAT_BUILD_TESTS=OFF \
  -DBOBCAT_BUILD_BENCH=OFF \
  -DBOBCAT_ENABLE_PGO=OFF \
  -DBOBCAT_TEST_HOOKS=OFF \
  -DBOBCAT_WARNINGS_AS_ERRORS=ON

cmake --build "$BUILD_DIR" --config Release --target bobcat --parallel "$JOBS"

if [ -f "$BUILD_DIR/libbobcat_static.a" ]; then
  cp -f "$BUILD_DIR/libbobcat_static.a" "$OUT_DIR/libbobcat.a"
elif [ -f "$BUILD_DIR/Release/libbobcat_static.a" ]; then
  cp -f "$BUILD_DIR/Release/libbobcat_static.a" "$OUT_DIR/libbobcat.a"
elif [ -f "$BUILD_DIR/Release/bobcat_static.lib" ]; then
  cp -f "$BUILD_DIR/Release/bobcat_static.lib" "$OUT_DIR/libbobcat.a"
else
  echo "error: built static library not found under $BUILD_DIR" >&2
  exit 1
fi

rm -rf "$BUILD_DIR"
echo "Built $OUT_DIR/libbobcat.a"
