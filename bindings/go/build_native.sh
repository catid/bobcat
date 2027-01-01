#!/usr/bin/env bash
set -euo pipefail

# Build static libbobcat.a (BOBCAT_2.0) and libbobcat_soft_decision.a (BOBCAT_SOFT_DECISION_1.0)
# via CMake with full per-TU ISA isolation strictly inside bindings/go/native/.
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
  -DBOBCAT_BUILD_SOFT_DECISION=ON \
  -DBOBCAT_BUILD_TESTS=OFF \
  -DBOBCAT_BUILD_BENCH=OFF \
  -DBOBCAT_ENABLE_PGO=OFF \
  -DBOBCAT_TEST_HOOKS=OFF \
  -DBOBCAT_WARNINGS_AS_ERRORS=ON

cmake --build "$BUILD_DIR" --config Release --target bobcat bobcat_soft_decision --parallel "$JOBS"

copy_archive() {
  local stem="$1"
  local dst="$2"
  if [ -f "$BUILD_DIR/lib${stem}.a" ]; then
    cp -f "$BUILD_DIR/lib${stem}.a" "$dst"
  elif [ -f "$BUILD_DIR/Release/lib${stem}.a" ]; then
    cp -f "$BUILD_DIR/Release/lib${stem}.a" "$dst"
  elif [ -f "$BUILD_DIR/Release/${stem}.lib" ]; then
    cp -f "$BUILD_DIR/Release/${stem}.lib" "$dst"
  else
    echo "error: built static library ${stem} not found under $BUILD_DIR" >&2
    exit 1
  fi
}

copy_archive "bobcat_static" "$OUT_DIR/libbobcat.a"
copy_archive "bobcat_soft_decision_static" "$OUT_DIR/libbobcat_soft_decision.a"

rm -rf "$BUILD_DIR"
echo "Built $OUT_DIR/libbobcat.a and $OUT_DIR/libbobcat_soft_decision.a"
