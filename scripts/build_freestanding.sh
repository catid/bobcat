#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-build-wasm}
mkdir -p "$out"
flags=(--target=wasm32 -std=c++20 -O3 -ffreestanding -nostdinc++ -fno-exceptions
       -fno-rtti -fno-lto -fno-strict-aliasing -fno-vectorize -fno-slp-vectorize
       -mbulk-memory -mno-relaxed-simd -Iinclude -Isrc/fec -DBOBCAT_WASM_ONLY
       -DBOBCAT_HAS_WASM32 -DBOBCAT_HAS_FEC_WASM_SIMD128 -DBOBCAT_STATIC)
for file in api; do
    "${CXX_WASM:-clang++-20}" "${flags[@]}" -c src/fec/$file.cpp -o "$out/$file.o"
done
"${CXX_WASM:-clang++-20}" "${flags[@]}" -msimd128 -x c++ -c src/fec/bobcat_fec_wasm_simd128.inl -o "$out/simd.o"
exports=()
while read -r sym; do exports+=("--export=$sym"); done <abi/exports.txt
"${WASM_LD:-wasm-ld-20}" --no-entry --strip-all -z stack-size=131072 --export-table --growable-table \
    --export=__heap_base --initial-memory=2097152 --export-memory "${exports[@]}" \
    "$out/api.o" "$out/simd.o" -o "$out/bobcat.wasm"
