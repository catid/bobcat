#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-build-wasm}
# Size-oriented builds use the same SIMD tier, ABI and linker settings.
case "${BOBCAT_WASM_SIZE:-0}" in
    0) opt=-O3 ;;
    1) opt=-Oz ;;
    *) echo 'Expected BOBCAT_WASM_SIZE=0 or 1' >&2; exit 2 ;;
esac
mkdir -p "$out"
flags=(--target=wasm32 -std=c++20 "$opt" -ffreestanding -nostdinc++ -fno-exceptions
       -fno-rtti -fno-lto -fno-strict-aliasing -fno-vectorize -fno-slp-vectorize
       -mbulk-memory -mno-relaxed-simd -Iinclude -Isrc/fec -DBOBCAT_WASM_ONLY
       -DBOBCAT_HAS_WASM32 -DBOBCAT_STATIC)
flags+=("-DBOBCAT_MAX_BLOCK=${BOBCAT_MAX_BLOCK:-65536}")
for regime in SHORT TBCC LDPC; do
    name="BOBCAT_ENABLE_REGIME_$regime"
    case "${!name:-ON}" in
        ON|1) flags+=("-D$name=1") ;;
        OFF|0) flags+=("-D$name=0") ;;
        *) echo "Expected ON, OFF, 1 or 0 for $name" >&2; exit 2 ;;
    esac
done
case "${2:-simd128}" in
    simd128)
        flags+=(-DBOBCAT_HAS_FEC_WASM_SIMD128)
        codec=simd
        source=src/fec/bobcat_fec_wasm_simd128.inl
        isa=(-msimd128) ;;
    scalar)
        flags+=(-DBOBCAT_HAS_FEC_SCALAR)
        codec=scalar
        source=src/fec/bobcat_fec_scalar.cpp
        isa=(-mno-simd128) ;;
    *) echo 'Expected simd128 or scalar' >&2; exit 2 ;;
esac
"${CXX_WASM:-clang++-20}" "${flags[@]}" -c src/fec/api.cpp -o "$out/api.o"
"${CXX_WASM:-clang++-20}" "${flags[@]}" "${isa[@]}" -x c++ -c "$source" -o "$out/$codec.o"
exports=()
while read -r sym; do exports+=("--export=$sym"); done <abi/exports.txt
"${WASM_LD:-wasm-ld-20}" --no-entry --strip-all --compress-relocations -z stack-size=131072 --export-table --growable-table \
    --export=__heap_base --initial-memory=2097152 --export-memory "${exports[@]}" \
    "$out/api.o" "$out/$codec.o" -o "$out/bobcat.wasm"
