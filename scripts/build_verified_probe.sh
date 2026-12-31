#!/usr/bin/env bash
# Build the same test application against two release archives, or its
# independent freestanding wasm32 verifier against an imported memory.
set -euo pipefail
cd "$(dirname "$0")/.."
out="${PROBE_DIR:-build-verified}"
mkdir -p "$out"
case "${1:-}" in
    native)
        flags=(-std=c++20 -Wall -Wextra -Werror -O3 -ffp-contract=off -Iinclude)
        if [[ $(uname -m) == aarch64 ]]; then flags+=(-march=armv8-a); fi
        "${CXX:-g++}" "${flags[@]}" tests/fec/verified_probe.cpp "${2:?candidate archive}" -o "$out/candidate"
        "${CXX:-g++}" "${flags[@]}" tests/fec/verified_probe.cpp "${3:?reference archive}" -o "$out/reference"
        ;;
    wasm)
        "${CXX_WASM:-clang++-20}" --target=wasm32 -Wall -Wextra -Werror -std=c++20 -O3 -ffreestanding \
            -nostdinc++ -fno-exceptions -fno-rtti -fno-lto -fno-vectorize -fno-slp-vectorize \
            -mbulk-memory -mno-relaxed-simd -c tests/fec/verified_probe.cpp -o "$out/verify.o"
        "${WASM_LD:-wasm-ld-20}" --no-entry --strip-all --import-memory --export=client_check \
            -z stack-size=0 "$out/verify.o" -o "$out/client.wasm"
        ;;
    *) echo 'Expected native or wasm' >&2; exit 2 ;;
esac
