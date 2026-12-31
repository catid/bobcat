#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
case "${1:-native}" in
    native)
        "${CXX:-g++}" -O2 -std=c++20 -Iinclude tests/fec/frame_probe.cpp build/libbobcat_static.a -o build/check
        ;;
    neon)
        flags=(-march=armv8-a+simd+nocrypto -O3 -std=c++20 -Iinclude -fno-exceptions -fno-rtti
               -fno-lto -fno-strict-aliasing -fno-tree-vectorize -fno-tree-slp-vectorize -DBOBCAT_HAS_FEC_NEON_V80)
        g++ "${flags[@]}" -ffixed-v{8..15} -c src/fec/bobcat_fec_neon_v80.cpp -o build/neon.o
        g++ "${flags[@]}" -mgeneral-regs-only -c src/fec/api.cpp -o build/api.o
        g++ "${flags[@]}" -mgeneral-regs-only -c src/fec/bobcat_fec_scalar.cpp -o build/scalar.o
        g++ "${flags[@]}" tests/fec/frame_probe.cpp build/{neon,scalar,api}.o -o build/check
        ;;
    wasm)
        scripts/build_freestanding.sh
        "${CXX_WASM:-clang++-20}" --target=wasm32 -O3 -std=c++20 -Iinclude -ffreestanding -nostdinc++ \
            -fno-exceptions -fno-rtti -fno-lto -mbulk-memory -c tests/fec/frame_probe.cpp -o build-wasm/probe.o
        "${WASM_LD:-wasm-ld-20}" --no-entry -z stack-size=131072 --strip-all --compress-relocations --initial-memory=2097152 \
            --export-memory --export=probe_log --export=short_transcript --export=transcript --export=measure --export=shape_count \
            --export=replay_input --export=replay_message --export=replay \
            --export=prepare build-wasm/{api,simd,probe}.o -o build/probe.wasm
        ;;
    *) echo 'Expected native, neon or wasm' >&2; exit 2 ;;
esac
